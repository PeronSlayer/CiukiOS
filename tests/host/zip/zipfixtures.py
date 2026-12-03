"""Deterministic ZIP fixture author for the ciukizip host tests (no commercial bytes).

Conventional archives come from the python zipfile module; the cases it cannot
produce (zip64 central records with tiny payloads, prepended stubs with either
offset convention, traditional PKWARE encryption, legacy/unsupported methods,
lying headers, hostile names) come from the small hand-written ZipBuilder below,
which follows the PKWARE APPNOTE.TXT record layouts.
"""
import io
import random
import struct
import zlib


def dos_datetime(y=2004, mo=12, d=25, h=13, mi=14, s=30):
    return ((h << 11) | (mi << 5) | (s // 2)), (((y - 1980) << 9) | (mo << 5) | d)


def crc32(b):
    return zlib.crc32(b) & 0xFFFFFFFF


def raw_deflate(data, level=6):
    c = zlib.compressobj(level, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()


_TAB = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = (_c >> 1) ^ 0xEDB88320 if _c & 1 else _c >> 1
    _TAB.append(_c)


class ZipCrypto:
    """Traditional PKWARE encryption (APPNOTE section 6.1)."""

    def __init__(self, password):
        self.k = [0x12345678, 0x23456789, 0x34567890]
        for ch in password:
            self._update(ch)

    def _update(self, c):
        k = self.k
        k[0] = (k[0] >> 8) ^ _TAB[(k[0] ^ c) & 0xFF]
        k[1] = ((k[1] + (k[0] & 0xFF)) * 134775813 + 1) & 0xFFFFFFFF
        k[2] = (k[2] >> 8) ^ _TAB[(k[2] ^ (k[1] >> 24)) & 0xFF]

    def encrypt(self, data):
        out = bytearray()
        for p in data:
            t = (self.k[2] & 0xFFFF) | 2
            out.append(p ^ (((t * (t ^ 1)) >> 8) & 0xFF))
            self._update(p)
        return bytes(out)


class Entry:
    def __init__(self, name, data=b"", method=8, flags=0, zip64=False, descriptor=False,
                 password=None, payload=None, crc=None, csize=None, usize=None,
                 date=None, attr=0, utf8=None, is_dir=False, extra=b"", local_extra=None, central_extra=None, local_date=None):
        self.name = name if isinstance(name, bytes) else name.encode("utf-8")
        self.data = data
        self.method = method
        self.flags = flags
        self.zip64 = zip64
        self.descriptor = descriptor
        self.password = password
        self.payload = payload      # raw bytes stored as the (compressed) body, overrides
        self.crc = crc
        self.csize = csize
        self.usize = usize
        self.date = date or dos_datetime()
        self.attr = attr
        self.utf8 = utf8
        self.is_dir = is_dir
        self.extra = extra          # appended to the local and the central extra field (fx-extractprogress)
        self.local_extra = local_extra      # when not None replaces `extra` in the local header only
        self.central_extra = central_extra  # when not None replaces `extra` in the central record only
        self.local_date = local_date        # (time, date) written in the local header only


def build(entries, zip64_eocd=False, comment=b"", stub=b"", adjust=False, extra_gap=b""):
    """Return stub + zip bytes.  adjust=True writes offsets relative to the file start
    (zip -A style); False leaves them relative to the zip data (plain `cat stub zip`)."""
    base = len(stub) if adjust else 0
    body = io.BytesIO()
    cd = io.BytesIO()
    for e in entries:
        if e.payload is not None:
            comp = e.payload
        elif e.method == 0:
            comp = e.data
        elif e.method == 8:
            comp = raw_deflate(e.data)
        else:
            comp = e.data
        crc = e.crc if e.crc is not None else crc32(e.data)
        usize = e.usize if e.usize is not None else len(e.data)
        flags = e.flags
        if e.utf8 or (e.utf8 is None and any(b >= 0x80 for b in e.name)):
            flags |= 0x800
        tm, dt = e.date
        if e.password is not None:
            flags |= 1
            rnd = random.Random(len(e.name) * 7 + len(e.data))
            hdr = bytes(rnd.randrange(256) for _ in range(11))
            check = ((tm >> 8) & 0xFF) if e.descriptor else (crc >> 24)
            hdr += bytes([check])
            zc = ZipCrypto(e.password)
            comp = zc.encrypt(hdr + comp)
        csize = e.csize if e.csize is not None else len(comp)
        if e.descriptor:
            flags |= 8
        offset = body.tell() + base
        ver = 45 if (e.zip64 or zip64_eocd) else 20
        name = e.name
        # local header
        if e.zip64:
            l_extra = struct.pack("<HHQQ", 1, 16, 0 if e.descriptor else usize,
                                  0 if e.descriptor else csize)
            l_crc, l_cs, l_us = (0 if e.descriptor else crc), 0xFFFFFFFF, 0xFFFFFFFF
        else:
            l_extra = b""
            l_crc, l_cs, l_us = (0, 0, 0) if e.descriptor else (crc, csize, usize)
        l_extra += e.extra if e.local_extra is None else e.local_extra
        ltm, ldt = e.local_date or (tm, dt)
        body.write(struct.pack("<IHHHHHIIIHH", 0x04034B50, ver, flags, e.method, ltm, ldt,
                               l_crc, l_cs & 0xFFFFFFFF, l_us & 0xFFFFFFFF, len(name), len(l_extra)))
        body.write(name)
        body.write(l_extra)
        body.write(comp)
        if e.descriptor:
            if e.zip64:
                body.write(struct.pack("<IIQQ", 0x08074B50, crc, csize, usize))
            else:
                body.write(struct.pack("<IIII", 0x08074B50, crc, csize, usize))
        # central record
        c_extra = b""
        c_cs, c_us, c_off = csize, usize, offset
        if e.zip64:
            c_extra = struct.pack("<HHQQQ", 1, 24, usize, csize, offset)
            c_cs = c_us = c_off = 0xFFFFFFFF
        c_extra += e.extra if e.central_extra is None else e.central_extra
        cd.write(struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 0x031E, ver, flags, e.method, tm, dt,
                             crc, c_cs & 0xFFFFFFFF, c_us & 0xFFFFFFFF, len(name), len(c_extra), 0, 0, 0,
                             e.attr, c_off & 0xFFFFFFFF))
        cd.write(name)
        cd.write(c_extra)
    body.write(extra_gap)
    cd_off = body.tell() + base
    cdb = cd.getvalue()
    out = io.BytesIO()
    out.write(body.getvalue())
    out.write(cdb)
    n = len(entries)
    if zip64_eocd:
        e64 = out.tell() + base
        out.write(struct.pack("<IQHHIIQQQQ", 0x06064B50, 44, 45, 45, 0, 0, n, n, len(cdb), cd_off))
        out.write(struct.pack("<IIQI", 0x07064B50, 0, e64, 1))
        out.write(struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, 0xFFFF, 0xFFFF, 0xFFFFFFFF, 0xFFFFFFFF, len(comment)))
    else:
        out.write(struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, n, n, len(cdb), cd_off, len(comment)))
    out.write(comment)
    return stub + out.getvalue()


def empty_archive(comment=b""):
    return struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, 0, 0, 0, 0, len(comment)) + comment


# ---- the data set ------------------------------------------------------------

def sample_payloads():
    r = random.Random(0xC1)
    return {
        "small": b"Hello, Ciuki!\r\n",
        "text": (b"The quick brown dog jumps over the lazy fox.\r\n" * 3000),
        "rand": bytes(r.randrange(256) for _ in range(100000)),
        "mixed": b"".join((b"line %d\r\n" % i) if i % 3 else bytes(r.randrange(256) for _ in range(40))
                          for i in range(4000)),
        "zeros": bytes(1 << 20),
    }


def write_large(path):
    """Stream >1 GiB of zeros into a ~1 MiB ZIP, never materializing expansion.

    Every member exceeds 256 MiB. ZIP64 extra data is exercised on the final
    entry; central ZIP32 fields are sufficient for the first three.
    """
    import zipfile
    chunk = bytes(1024 * 1024)
    sizes = [256 * 1024 * 1024 + 1] * 4
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for i, size in enumerate(sizes):
            info = zipfile.ZipInfo("large%d.bin" % i)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            with archive.open(info, "w", force_zip64=(i == 3)) as output:
                for _ in range(size // len(chunk)):
                    output.write(chunk)
                output.write(chunk[:size % len(chunk)])
    return sizes


def extra_timestamp(mtime, flags=1, local=False):
    """Info-ZIP extended timestamp (0x5455): flags byte, then the mtime as a 32-bit UTC count."""
    return struct.pack("<HHBI", 0x5455, 5, flags, mtime)


def extra_ntfs(mtime_unix, atime_unix=None, ctime_unix=None):
    """NTFS extra field (0x000a), APPNOTE 4.5.5: 4 reserved bytes, tag 1 (24 bytes) of three FILETIMEs."""
    def ft(t):
        return (t * 10000000 + 116444736000000000)
    return struct.pack("<HHIHHQQQ", 0x000A, 32, 0, 1, 24, ft(mtime_unix),
                       ft(atime_unix if atime_unix is not None else mtime_unix),
                       ft(ctime_unix if ctime_unix is not None else mtime_unix))

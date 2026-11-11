"""Wang/Kodak Imaging annotation fixtures (TIFF tag 32932) for fx-bc-ax9.

An independent Python writer and parser of the eiStream annotation layout
as ORPALIS WangTagReading (2017) documents it: a 4-byte zero header, the
INT size (1 = 32-bit Intel), then blocks of (type, size, data): 2 default
named block, 5 OIAN_MARK_ATTRIBUTES (164 bytes) starting a mark, 6 a named
block of the current mark (8-byte name, data size, then the data).
"""
# SPDX-License-Identifier: MIT
import struct

LINE, FREEHAND, HOLLOW, FILLED, TEXT, TEXT_FILE, STAMP, NOTE = 3, 4, 5, 6, 7, 8, 9, 10
REFERENCE, POLYGON, FILLED_POLYGON = 2, 14, 15


def attributes(kind, bounds, color1=0, color2=0, highlight=0, width=1, visible=1, face=b"Arial", height=12):
    """OIAN_MARK_ATTRIBUTES, 32-bit: uType, lrBounds, rgbColor1/2 (RGBQUAD,
    blue first), bHighlighting, bTransparent, uLineSize, 2 reserved, LOGFONT
    (60 bytes), reserved, time, bVisible, dwReserved4, lReserved[10]."""
    def quad(rgb):
        return bytes((rgb & 255, (rgb >> 8) & 255, (rgb >> 16) & 255, 0))
    logfont = struct.pack("<iiiii8B", height, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0) + face.ljust(32, b"\0")
    record = (struct.pack("<I4i", kind, *bounds) + quad(color1) + quad(color2) +
              struct.pack("<5I", highlight, 0, width, 0, 0) + logfont +
              struct.pack("<IIII", 0, 946684800, visible, 0x0FF83F) + bytes(40))
    assert len(record) == 164
    return record


def named(kind, name, data):
    return struct.pack("<II", kind, 12) + name.ljust(8, b"\0") + struct.pack("<I", len(data)) + data


def points(pairs):
    return struct.pack("<II", len(pairs), len(pairs)) + b"".join(struct.pack("<ii", x, y) for x, y in pairs)


def text(value, orientation=0, scale=1000):
    data = value + b"\0"
    return struct.pack("<iIII", orientation, 1000, scale, len(data)) + data


def block(marks):
    """marks: list of (attributes, [(name, data), ...])."""
    out = struct.pack("<II", 0, 1) + named(2, b"OiGroup", b"[Untitled]\0") + named(2, b"OiIndex", str(len(marks)).encode() + b"\0")
    for index, (record, blocks) in enumerate(marks):
        out += struct.pack("<II", 5, 164) + record
        out += named(6, b"OiGroup", b"[Untitled]\0") + named(6, b"OiIndex", str(index).encode() + b"\0")
        for name, data in blocks:
            out += named(6, name, data)
    return out


def parse(data):
    """Independent reader: a list of marks as dictionaries."""
    assert data[:4] == b"\0\0\0\0", "reserved header"
    assert struct.unpack_from("<I", data, 4)[0] == 1, "32-bit Intel form"
    at, marks, defaults = 8, [], {}
    while at < len(data):
        kind, size = struct.unpack_from("<II", data, at)
        at += 8
        if kind == 5:
            assert size == 164
            record = data[at:at + 164]
            fields = struct.unpack_from("<I4i", record)
            marks.append({"type": fields[0], "bounds": fields[1:5],
                          "color1": record[22] << 16 | record[21] << 8 | record[20],
                          "color2": record[26] << 16 | record[25] << 8 | record[24],
                          "highlight": struct.unpack_from("<I", record, 28)[0],
                          "width": struct.unpack_from("<I", record, 36)[0],
                          "face": record[76:108].split(b"\0")[0],
                          "visible": struct.unpack_from("<I", record, 116)[0],
                          "reserved4": struct.unpack_from("<I", record, 120)[0],
                          "record": record, "blocks": []})
            at += 164
        else:
            assert kind in (2, 6) and size == 12, (kind, size)
            name = data[at:at + 8].rstrip(b"\0")
            length = struct.unpack_from("<I", data, at + 8)[0]
            value = data[at + 12:at + 12 + length]
            assert len(value) == length
            at += 12 + length
            if kind == 2:
                defaults[name] = value
            else:
                marks[-1]["blocks"].append((name, value))
    for mark in marks:
        names = [n for n, _ in mark["blocks"]]
        assert names[:2] == [b"OiGroup", b"OiIndex"], names
        for name, value in mark["blocks"]:
            if name == b"OiAnoDat" and mark["type"] in (LINE, FREEHAND, POLYGON, FILLED_POLYGON):
                most, used = struct.unpack_from("<II", value)
                assert len(value) == 8 + 8 * most and used <= most
                left, top = mark["bounds"][:2]
                mark["points"] = [(left + x, top + y) for x, y in
                                  (struct.unpack_from("<ii", value, 8 + 8 * i) for i in range(used))]
            if name == b"OiAnText":
                length = struct.unpack_from("<I", value, 12)[0]
                mark["text"] = value[16:16 + length].split(b"\0")[0]
                mark["orientation"] = struct.unpack_from("<i", value)[0]
    assert b"OiGroup" in defaults and b"OiIndex" in defaults
    return marks


def imported_marks():
    """Page 0 of wang.tif: every mark type the Viewer edits, a kept image
    reference, a hyperlink, a long note and a hidden mark."""
    long_note = b"Long note " + b"x" * 290
    return [
        (attributes(LINE, (10, 10, 41, 21), 0x0000FF, width=3), [(b"OiAnoDat", points([(0, 0), (30, 10)]))]),
        (attributes(FREEHAND, (50, 5, 71, 26), 0x00A000, width=2), [(b"OiAnoDat", points([(0, 0), (10, 20), (20, 0)]))]),
        (attributes(HOLLOW, (5, 40, 36, 61), 0xFF0000, width=2), []),
        (attributes(FILLED, (40, 40, 61, 51), 0x000080), []),
        (attributes(FILLED, (70, 40, 101, 51), 0xFFFF00, highlight=1), []),
        (attributes(TEXT, (5, 65, 81, 81), 0x800000), [(b"OiAnText", text(b"Typed")),
                                                       (b"OiHypLnk", struct.pack("<ii", 1, 4) + b"a.ti" + struct.pack("<i", 0) + struct.pack("<i", 0) + struct.pack("<i", 1))]),
        (attributes(STAMP, (90, 65, 131, 81), 0xC00000), [(b"OiAnText", text(b"APPROVED"))]),
        (attributes(NOTE, (5, 85, 96, 96), 0xFFFF80, 0x000000), [(b"OiAnText", text(long_note))]),
        (attributes(REFERENCE, (100, 5, 121, 26)), [(b"OiFilNam", b"C:\\IMAGES\\LOGO.TIF\0"),
                                                    (b"OiAnoDat", struct.pack("<14i", 1, 1000, 200, 200, 200, 200, 0, 0, 0, 0, 0, 0, 0, 0))]),
        (attributes(HOLLOW, (100, 30, 111, 41), 0x00FF00, visible=0), []),
        (attributes(POLYGON, (110, 50, 131, 61), 0x0000FF), [(b"OiAnoDat", points([(0, 0), (20, 0), (10, 10)]))]),
    ], long_note


def sixteen_bit():
    """A Windows 3.1 (16-bit INT) block: kept, never edited."""
    return struct.pack("<II", 0, 0) + struct.pack("<II", 2, 16) + b"OiGroup\0" + struct.pack("<II", 11, 0) + b"[Untitled]\0"


def tiff(pages):
    """Little-endian RGB strip TIFF; pages: (width, height, rgb bytes, annotation block or None)."""
    data = bytearray(b"II*\0\0\0\0\0")
    previous = 4
    for width, height, rgb, notes in pages:
        pixel_at = len(data)
        data += rgb + (b"\0" if len(rgb) % 2 else b"")
        notes_at = len(data)
        if notes:
            data += notes + (b"\0" if len(notes) % 2 else b"")
        bps_at = len(data)
        data += struct.pack("<HHH", 8, 8, 8)
        entries = [(256, 4, 1, width), (257, 4, 1, height), (258, 3, 3, bps_at), (259, 3, 1, 1), (262, 3, 1, 2),
                   (273, 4, 1, pixel_at), (277, 3, 1, 3), (278, 4, 1, height), (279, 4, 1, len(rgb)), (284, 3, 1, 1)]
        if notes:
            entries.append((32932, 1, len(notes), notes_at))
        ifd = len(data)
        struct.pack_into("<I", data, previous, ifd)
        data += struct.pack("<H", len(entries))
        for tag, kind, count, value in entries:
            payload = struct.pack("<H", value) + b"\0\0" if kind == 3 and count == 1 else struct.pack("<I", value)
            data += struct.pack("<HHI", tag, kind, count) + payload
        previous = len(data)
        data += b"\0\0\0\0"
    return bytes(data)


def write(folder):
    width, height = 140, 100
    rgb = bytes(255 if (x // 10 + y // 10) % 2 else 230 for y in range(height) for x in range(width) for _ in range(3))
    marks, long_note = imported_marks()
    page0 = block(marks)
    (folder / "wang.tif").write_bytes(tiff([(width, height, rgb, page0), (20, 10, bytes(600), None),
                                            (20, 10, bytes([90]) * 600, sixteen_bit())]))
    return page0, long_note

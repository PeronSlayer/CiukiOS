"""Accessories recovered from the 0.8 line: engines, windows, renders, registration."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import importlib.util as _review_util  # optional PNG review copies (frame_review.py, any import mode)
_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)
capture = _review.capture

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c", "apps/libdeskui/menu.c",
           "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c", "apps/libdeskui/textarea.c", "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c",
           "apps/desktop/compositor.c", "apps/desktop/theme.c", "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]
INCLUDES = ["-I", str(ROOT / "apps/accessories"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"),
            "-I", str(ROOT / "src/kernel/include")]
ACC = "apps/accessories/"
VIEWER_WRAP_FLAGS = [f"-Wl,--wrap={call}" for call in
                     ("fwrite", "fflush", "fsync", "fclose", "rename", "mkstemp", "close", "remove", "stat",
                      "malloc", "calloc", "realloc", "free")]


def viewer_fixture(path):
    """Independent, asymmetric RGB fixture shared by both Viewer callers."""
    from PIL import Image
    image = Image.new("RGB", (47, 31))
    image.putdata([((x * 5 + y * 3) % 256, (x * 2 + y * 7) % 256,
                    (x * 3 + y * 4 + x * y % 11) % 256)
                   for y in range(31) for x in range(47)])
    image.save(path)
    return path.read_bytes()


def imaging_fixtures(folder):
    from PIL import Image, TiffImagePlugin
    folder.mkdir()
    first = Image.new("RGB", (139, 97))
    first.putdata([((x * 13) % 256, (y * 19) % 256, (x * 7 + y * 11) % 256) for y in range(97) for x in range(139)])
    second = Image.new("RGB", (11, 17), (20, 80, 160))
    expected = {}
    for compression in ("raw", "packbits", "tiff_lzw"):
        first.save(folder / f"{compression}.tif", save_all=True, append_images=[second], compression=compression)
        expected[f"{compression}-0.png"] = first.copy()
        expected[f"{compression}-1.png"] = second.copy()
    transpose = (None, Image.Transpose.FLIP_LEFT_RIGHT, Image.Transpose.ROTATE_180, Image.Transpose.FLIP_TOP_BOTTOM,
                 Image.Transpose.TRANSPOSE, Image.Transpose.ROTATE_270, Image.Transpose.TRANSVERSE, Image.Transpose.ROTATE_90)
    for orientation in range(1, 9):
        tags = TiffImagePlugin.ImageFileDirectory_v2()
        tags[274] = orientation
        first.save(folder / f"orientation-{orientation}.tif", tiffinfo=tags)
        expected[f"orientation-{orientation}-0.png"] = first.copy() if orientation == 1 else first.transpose(transpose[orientation - 1])
    large = Image.new("RGB", (223, 127))
    large.putdata([((x * 37 + y * 71) % 256, (x * y + y * 17) % 256, (x * 71 + y * 97) % 256) for y in range(127) for x in range(223)])
    large.save(folder / "large-lzw.tif", compression="tiff_lzw")
    expected["large-lzw-0.png"] = large
    for name, mode, compression in (("bilevel", "1", "packbits"), ("palette", "P", "tiff_lzw")):
        converted = first.convert(mode)
        converted.save(folder / f"{name}.tif", compression=compression)
        expected[f"{name}-0.png"] = converted.convert("RGB")
    for compression in ("group3", "group4", "tiff_ccitt"):
        for variant in ("pattern", "white", "black"):
            fax = first.convert("1") if variant == "pattern" else Image.new("1", (139, 97), 255 if variant == "white" else 0)
            name = f"fax-{compression}-{variant}"
            fax.save(folder / f"{name}.tif", compression=compression)
            expected[f"{name}-0.png"] = fax.convert("RGB")
    for name, compression, tags in (
        ("fax-mixed", "group3", {292: 1}),
        ("fax-mixed-padded", "group3", {292: 5}),
        ("fax-reverse", "group4", {266: 2}),
        ("fax-strips", "group4", {278: 13}),
    ):
        fax = first.convert("1")
        fax.save(folder / f"{name}.tif", compression=compression, tiffinfo=tags)
        # Read back independently: libtiff may select a different strip size.
        with Image.open(folder / f"{name}.tif") as check:
            expected[f"{name}-0.png"] = check.convert("RGB")
    fax = Image.new("1", (5301, 11), 255)
    fax.save(folder / "fax-makeup.tif", compression="group4")
    expected["fax-makeup-0.png"] = fax.convert("RGB")
    tiff_variants(folder, first, expected)
    return expected


def tiff_variants(folder, first, expected):
    """fx-bc-ax9: tiled TIFF, LZW with the horizontal predictor and both JPEG
    forms. libtiff's own tiffcp writes the tiled and new-style JPEG files;
    old-style JPEG files wrap a libjpeg (Pillow) stream as TIFF 6.0 section
    22 describes. Every expected page is decoded by Pillow/libtiff/libjpeg,
    independently of the Viewer's stb_image JPEG decoder. The list of names
    goes to variants.lst for the C harness."""
    import shutil
    import struct
    from PIL import Image
    names = []
    tiffcp = shutil.which("tiffcp")
    if tiffcp:
        sources = {"rgb": first, "gray": first.convert("L"), "bilevel": first.convert("1")}
        for kind, image in sources.items():
            image.save(folder / f"variant-{kind}.src", "TIFF")
        for name, kind, args in (
                ("tiled-raw", "rgb", ["-c", "none", "-t", "-w", "16", "-l", "16"]),
                ("tiled-packbits", "rgb", ["-c", "packbits", "-t", "-w", "32", "-l", "16"]),
                ("tiled-lzw-predictor", "rgb", ["-c", "lzw:2", "-t", "-w", "48", "-l", "32"]),
                ("tiled-gray-lzw-predictor", "gray", ["-c", "lzw:2", "-t", "-w", "16", "-l", "16"]),
                ("tiled-g4", "bilevel", ["-c", "g4", "-t", "-w", "32", "-l", "32"]),
                ("tiled-g3-2d", "bilevel", ["-c", "g3:2d", "-t", "-w", "16", "-l", "16"]),
                ("strips-gray-lzw-predictor", "gray", ["-c", "lzw:2", "-r", "7"]),
                ("jpeg-tiled-ycbcr", "rgb", ["-c", "jpeg:90", "-t", "-w", "32", "-l", "32"]),
                ("jpeg-tiled-rgb", "rgb", ["-c", "jpeg:r:90", "-t", "-w", "16", "-l", "16"]),
                ("jpeg-strips-ycbcr", "rgb", ["-c", "jpeg:90", "-r", "16"]),
                ("jpeg-strips-gray", "gray", ["-c", "jpeg:90", "-r", "8"])):
            subprocess.run([tiffcp, *args, str(folder / f"variant-{kind}.src"), str(folder / f"{name}.tif")],
                           check=True, capture_output=True)
            with Image.open(folder / f"{name}.tif") as check:
                if name.startswith("tiled"):
                    assert 322 in check.tag_v2, name
                expected[f"{name}-0.png"] = check.convert("RGB")
            names.append(name)
    # Old-style JPEG (compression 6) from a restart-marked 4:2:0 JPEG.
    import io
    stream = io.BytesIO()
    first.save(stream, "JPEG", quality=90, subsampling=2, restart_marker_rows=1)
    jpeg = stream.getvalue()
    with Image.open(io.BytesIO(jpeg)) as check:
        reference = check.convert("RGB")
    segments, at = [], 2
    while jpeg[at + 1] != 0xDA:
        length = struct.unpack(">H", jpeg[at + 2:at + 4])[0]
        segments.append((jpeg[at + 1], jpeg[at + 4:at + 2 + length]))
        at += 2 + length
    scan_start = at + 2 + struct.unpack(">H", jpeg[at + 2:at + 4])[0]
    scan = jpeg[scan_start:jpeg.rindex(b"\xff\xd9")]
    width, height = first.size

    def tiff(tags, blobs):
        """Little-endian TIFF: blobs first, one IFD; tags reference blobs by
        ('blob', index) or carry (type, values)."""
        data = bytearray(b"II*\0\0\0\0\0")
        where = []
        for blob in blobs:
            where.append(len(data))
            data += blob + (b"\0" if len(blob) % 2 else b"")
        entries = []
        for tag, (kind, values) in sorted(tags.items()):
            values = [where[v[1]] if isinstance(v, tuple) else v for v in values]
            fmt = {3: "<H", 4: "<I"}[kind]
            payload = b"".join(struct.pack(fmt, v) for v in values)
            entries.append((tag, kind, len(values), payload))
        ifd = len(data)
        extra = ifd + 2 + 12 * len(entries) + 4
        table, tail = bytearray(struct.pack("<H", len(entries))), bytearray()
        for tag, kind, count, payload in entries:
            if len(payload) <= 4:
                table += struct.pack("<HHI", tag, kind, count) + payload.ljust(4, b"\0")
            else:
                table += struct.pack("<HHII", tag, kind, count, extra + len(tail))
                tail += payload + (b"\0" if len(payload) % 2 else b"")
        table += b"\0\0\0\0"
        struct.pack_into("<I", data, 4, ifd)
        return bytes(data + table + tail)

    common = {256: (4, [width]), 257: (4, [height]), 258: (3, [8, 8, 8]), 259: (3, [6]),
              262: (3, [6]), 277: (3, [3]), 530: (3, [2, 2])}
    header = jpeg[:scan_start]
    variants = {
        "ojpeg-jif-whole": ({**common, 273: (4, [("blob", 0)]), 278: (4, [height]), 279: (4, [len(jpeg)]),
                             513: (4, [("blob", 0)]), 514: (4, [len(jpeg)])}, [jpeg]),
        "ojpeg-jif-header": ({**common, 273: (4, [("blob", 1)]), 278: (4, [height]), 279: (4, [len(scan)]),
                              513: (4, [("blob", 0)]), 514: (4, [len(header)])}, [header, scan]),
    }
    # Tables from the DQT/DHT segments, one set per component; strips are
    # the restart intervals with their RST markers removed (libtiff inserts
    # them back when it assembles the stream).
    quant, huff = {}, {}
    for marker, body in segments:
        at = 0
        while marker == 0xDB and at < len(body):
            quant[body[at] & 15] = body[at + 1:at + 65]
            at += 65
        while marker == 0xC4 and at < len(body):
            count = sum(body[at + 1:at + 17])
            huff[body[at] >> 4, body[at] & 15] = body[at + 1:at + 17 + count]
            at += 17 + count
    pieces, start = [], 0
    for i in range(len(scan) - 1):
        if scan[i] == 0xFF and 0xD0 <= scan[i + 1] <= 0xD7:
            pieces.append(scan[start:i])
            start = i + 2
    pieces.append(scan[start:])
    tables = [quant[0], quant[1], quant[1], huff[0, 0], huff[0, 1], huff[0, 1], huff[1, 0], huff[1, 1], huff[1, 1]]
    blobs = tables + pieces
    variants["ojpeg-tables-restart"] = ({**common, 512: (3, [1]), 273: (4, [("blob", 9 + i) for i in range(len(pieces))]),
                                         278: (4, [16]), 279: (4, [len(p) for p in pieces]),
                                         519: (4, [("blob", 0), ("blob", 1), ("blob", 2)]),
                                         520: (4, [("blob", 3), ("blob", 4), ("blob", 5)]),
                                         521: (4, [("blob", 6), ("blob", 7), ("blob", 8)])}, blobs)
    assert len(pieces) == (height + 15) // 16
    for name, (tags, blobs) in variants.items():
        (folder / f"{name}.tif").write_bytes(tiff(tags, blobs))
        expected[f"{name}-0.png"] = reference.copy()
        names.append(name)
    (folder / "variants.lst").write_text("".join(n + "\n" for n in names))


TESTS = {
    "calc": [ACC + "calc_model.c", ACC + "calc_view.c"],
    "clock": [ACC + "clock_model.c", ACC + "clock_view.c"],
    "viewer": [ACC + "viewer_model.c", ACC + "viewer_view.c", ACC + "viewer_wang.c", ACC + "viewer_stb.c", ACC + "scan.c", ACC + "wallpaper.c", "apps/desktop/settings.c", "apps/desktop/protocol.c"],
    "help": [ACC+n for n in ("help_topics.c","help_view.c","help_navigation.c","help_wizard.c","helpfile.c","help_hlp.c","help_chm.c","help_markup.c","help_render.c","viewer_stb.c")]
            + ["sdk/win32/lz32/mspack/chmd.c","sdk/win32/lz32/mspack/lzxd.c"],
    "logview": [ACC + "logview_model.c", ACC + "logview_view.c"],
    "quickview": [ACC + "quickview_model.c", ACC + "quickview_view.c", ACC + "quickview_version.c", ACC + "viewer_model.c", ACC + "viewer_stb.c"],
    "mixer": [ACC + "mixer_view.c"],
    "mplayer": ["apps/mplayer/model.c", "apps/libdeskui/mediaobj.c"],
    "mixer_queue": ["apps/desktop/settings_io.c"],
    "recorder": ["apps/libdeskui/mediaobj.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "apps/desktop/protocol.c", "apps/wordpad/ole.c", ACC + "recorder.c", ACC + "recorder_wav.c", "sdk/win32/codecs/pcm.c", "sdk/win32/codecs/adpcm.c"],
    "cdplayer": [],
    "charmap": [ACC + "charmap_view.c", ACC + "charmap_model.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c"],
    "keymap": [],
    # fx-net-scope: Direct Cable Connection; node status is checked against the production netshare responder.
    "dcc": [ACC + "dcc_model.c", ACC + "dcc_view.c", "apps/netshare/browser.c", "apps/netshare/config.c", "apps/netshare/secrets.c", "apps/netshare/auth.c"],
    # fx-bc-nw5: the Dial-Up Server window over a model of the kernel answer slot.
    "dunsrv": [ACC + "dunsrv_model.c", ACC + "dunsrv_view.c"],
    # fx-bc-acc1 SY-9: System Configuration's Signature Verification and Version Conflicts pages over a drive fixture.
    "msconfig": [ACC + "msconfig_model.c", ACC + "msconfig_view.c", "apps/sysrecovery/sigverif.c", "apps/sysrecovery/vcm.c",
                 "apps/sysrecovery/sfc.c", "apps/sysrecovery/bootcfg.c", "src/kernel/lib/sha256.c"],
    # fx-bc-ux1: the CiukiOS Update centre (SY-14) and Welcome to CiukiOS (BT-14).
    "update": [ACC + "update_centre.c", ACC + "update_view.c"],
    "welcome": [ACC + "welcome_view.c"],
}
# Renders of the current libdeskui look (f2-31 toolkit plus the paint hook), from
# fixed data in the *_test.c programs. The toolkit restyle (wt/ui-look) changes
# them deliberately: re-pin from the first run on the restyled toolkit.
# fx-mmfm: EN/IT Properties/Advanced/Other and Recorder Edit/Help reviewed by eye.
RENDERS = {
    "calc-grouped-memory.xrgb": "PIN-FROM-FIRST-RUN",
    "calc-initial.xrgb": "PIN-FROM-FIRST-RUN",
    "calc-scientific.xrgb": "PIN-FROM-FIRST-RUN",
    "calc-scientific-bin.xrgb": "PIN-FROM-FIRST-RUN",
    "charmap.xrgb": "PIN-FROM-FIRST-RUN",
    "charmap-latin1.xrgb": "PIN-FROM-FIRST-RUN",
    "charmap-cyrillic-serif.xrgb": "PIN-FROM-FIRST-RUN",
    "clock-initial.xrgb": "PIN-FROM-FIRST-RUN",
    "clock-noon.xrgb": "PIN-FROM-FIRST-RUN",
    "help-index.xrgb": "PIN-FROM-FIRST-RUN",
    "help-search.xrgb": "PIN-FROM-FIRST-RUN",
    "help-shortcuts.xrgb": "PIN-FROM-FIRST-RUN",
    "help-welcome.xrgb": "PIN-FROM-FIRST-RUN",
    "logview-boot.xrgb": "PIN-FROM-FIRST-RUN",
    "logview-crash.xrgb": "PIN-FROM-FIRST-RUN",
    "quickview-text.xrgb": "PIN-FROM-FIRST-RUN",
    "quickview-page.xrgb": "PIN-FROM-FIRST-RUN",
    "quickview-picture.xrgb": "PIN-FROM-FIRST-RUN",
    "quickview-program.xrgb": "PIN-FROM-FIRST-RUN",
    "dcc-setup.xrgb": "PIN-FROM-FIRST-RUN",
    "dcc-parallel.xrgb": "PIN-FROM-FIRST-RUN",
    "dcc-guest-connected.xrgb": "PIN-FROM-FIRST-RUN",
    "dcc-host-waiting.xrgb": "PIN-FROM-FIRST-RUN",
    "dunsrv-idle.xrgb": "PIN-FROM-FIRST-RUN",
    "dunsrv-password.xrgb": "PIN-FROM-FIRST-RUN",
    "dunsrv-server-type.xrgb": "PIN-FROM-FIRST-RUN",
    "dunsrv-connected.xrgb": "PIN-FROM-FIRST-RUN",
    "dunsrv-admin.xrgb": "PIN-FROM-FIRST-RUN",
    "msconfig-sigverif.xrgb": "PIN-FROM-FIRST-RUN",
    "msconfig-vcm.xrgb": "e8c6f5c907ce3968d61ef460d3e4122c0be41af0b31954b45c6244d2b556e9ac",
    "update-empty.xrgb": "PIN-FROM-FIRST-RUN",
    "update-ready.xrgb": "PIN-FROM-FIRST-RUN",
    "update-admin.xrgb": "PIN-FROM-FIRST-RUN",
    "update-staged.xrgb": "PIN-FROM-FIRST-RUN",
    "update-close-wait.xrgb": "PIN-FROM-FIRST-RUN",   # fx-areafix-life2
    # fx-updateux: reviewed EN/IT, Ciuki Blue/Platinum, all six installation states.
    "update-en-ciuki-blue-copy.xrgb": "181b5c5f71f4e654bb79e5c4928c823fa0e5af5ce3bf8f7df0835903fdfe60db",
    "update-en-ciuki-blue-done.xrgb": "48fccb61962c8c9c88bcf7d939b833be978fa8d52449e66c67a7be1a76cd572e",
    "update-en-ciuki-blue-failed.xrgb": "d0eaf434ef16530b8a4aa137d7ee80161798c412a2c7d6aad1ec9b69fae794b2",
    "update-en-ciuki-blue-finalize.xrgb": "fd5df930c586d65d8cebe6d592eca328c244646665c6fdb186f99364337877c3",
    "update-en-ciuki-blue-pending.xrgb": "6c8b35d9efaff66771b2c514130373cf8c7768db337db07b9ba4101ff6acb6e3",
    "update-en-ciuki-blue-verify.xrgb": "fa8e8839c568d99ff18a06a82f86b1c1658e59a8379d0ee51da7cb907a587e07",
    "update-en-platinum-copy.xrgb": "05e6717bb733dd4e239ffbd13d759b458b0a1131223e1b9e6913b87589edf21b",
    "update-en-platinum-done.xrgb": "3e3fc4b8573cf00050b0b7750b1b7f4375015d4bc1c7c04da303348e1c0e698a",
    "update-en-platinum-failed.xrgb": "bdeec0cef382f812c7fa92bb42c194d0add2017c03c71aa651f6968950ca74d0",
    "update-en-platinum-finalize.xrgb": "0e87d64a9d584450bcafe10abcd6464b3313a7b1a7cd99cdd2080d109d56c8ec",
    "update-en-platinum-pending.xrgb": "aa70f861d9dd9e438da099b04c7877a8b3829995682271d8f2c55ffd036bbad1",
    "update-en-platinum-verify.xrgb": "9a352d357fcbc465d890a1a5b215acd3cd478828739bc637b2c37e54936af8cc",
    "update-it-ciuki-blue-copy.xrgb": "873a0a065ef0117ae13621a187e4a9f068e08787acdec09875ac2b325334eb37",
    "update-it-ciuki-blue-done.xrgb": "1917b37bde92c964a0460a6ba6f8f943e6d2bb854b00e6a7576814f251df7212",
    "update-it-ciuki-blue-failed.xrgb": "a11216adb57ed28c8900513c375832c13ab9263b991f9875510b0352655cece7",
    "update-it-ciuki-blue-finalize.xrgb": "bfc57e6f51e52f541d462528cece82b6432d126450f349905512c2d0232d63c8",
    "update-it-ciuki-blue-pending.xrgb": "dd06c3e99d6ba6ab9772f03d1a81175426ec9f0e32b863cd643c2875bc86f9c5",
    "update-it-ciuki-blue-verify.xrgb": "7e14babd2b11433246b530ffcf5d8181a01414390651004eeb75ea766fe053ff",
    "update-it-platinum-copy.xrgb": "a306f85c1d52baf27d36075746bfdab5dd6eab43edcf7a425ad8e9bc9fc2dccd",
    "update-it-platinum-done.xrgb": "6741f29ee9405c3aa69dfce0e932af5ea9e928b0e09dfc4edf590a907e9a9c96",
    "update-it-platinum-failed.xrgb": "81b0598b85a6b93b6e1449876c322690dc21da0c82fa3471245ef1eb7911bf14",
    "update-it-platinum-finalize.xrgb": "54f7374cec8fcbcd8c09d58acbbbe78144d53e9eb5f1cc8d796768cf4d33a9ac",
    "update-it-platinum-pending.xrgb": "53863ed4e41f3a0f65f6e46471e2fa15ead0a59e9584040a458024475f08d2e3",
    "update-it-platinum-verify.xrgb": "5c8070f3f2c86861a36c76541da8333acebe8012841f58100db28e4e9a441074",
    "welcome-home.xrgb": "PIN-FROM-FIRST-RUN",
    "welcome-register.xrgb": "PIN-FROM-FIRST-RUN",
    "welcome-tour.xrgb": "PIN-FROM-FIRST-RUN",
    "mixer-default.xrgb": "2cebf56fb9152e6e1c02343acda40eea2027fc83bea4d3d207c5de5470471450",
    "mixer-muted.xrgb": "bcb94fb04ac3b55141f9fdef685318fc38f18b4e6e239d1a1b2b75eb3b54a1fe",
    "recorder-recording.xrgb": "bdfcb06c996e4b73d858cd3fc312cf085ec297567fdbd201dd710f2dc83bbe04",
    "recorder-effects.xrgb": "e005d56d4557382d83becc99a2a622155e9a4558372cf7a8d6bf5d2948acd6e1",
    "recorder-no-inputs.xrgb": "93de2ccf01dea9a404f44f862eb33d1db3af514f7e7158b434a45df91be1fbc1",
    "viewer-empty.xrgb": "63ff19716c9bcab2e9755073c7586503102ac34d4dd31dda60ec05ccc7e61b9f",
    "viewer-rotated.xrgb": "76d4a6c78204c37d33571fe5efb83f5c655100453db36eacd7c6be125d93b607",
    "viewer-jpeg-300.xrgb": "ff70b42b23b933d5f2bcca00db88fbf23154883abdcd490a0dd1dd17b883197f",
    "viewer-wallpaper-fit.xrgb": "75c3fb4460e451545dfc89d8339cd08012b4e16ea217cd15ec49668dfd9efbdd",
    # fx-bc-ax9: the TIFF fixture folder holds more files (count only); the
    # Wang marks, selection and Annotation menu frames were reviewed.
    "viewer-tiff-thumbnails.xrgb": "e185056146b6d252f1139bef7739ffedd00616c206b91415731cce851beaf8e2",
    "viewer-tiff-annotation.xrgb": "5dfd0292cbc8b9dd863272e03f67c34cc5ad0a267ac3755e0c96b390f8aa877b",
    "viewer-wang-marks.xrgb": "cd34677fb4a5b166d0a43f5a93ca9a38c4ac3ec895d572932a0dd16a6f3e1887",
    "viewer-wang-selected.xrgb": "a92d75782b7eb5af1d8c238294cc7628afbb1d165aee032019ab7273d01fc75b",
    "viewer-annotation-menu.xrgb": "97100e146a582e767800012109d48327a69d9d28ed82d2b16dd3efcb3fc883bb",
    "viewer-source.xrgb": "a009d69ffa91b4c4bad95d40a0f83d4f0f097ff5a21f4261674e9d8d64ceb4f6",
    "mixer-advanced-en.xrgb": "37f3d290a407dd1698220d2fba62079e734e05bbd2823a3d4092cd8fe836e90e",
    "mixer-advanced-it.xrgb": "512545ebca0af9e360931c91d434cff9fa514078d6147a72018dbb1f6d1baa35",
    "mixer-other-en.xrgb": "b8c6c1fa1b07dd7de2ab876908a349cea4e667a6460b450e03d7f9ebafcb7085",
    "mixer-other-it.xrgb": "85c2f6498378901631705070e14b2b324d1f6292811bb89205d881a146852a22",
    "mixer-other-properties-en.xrgb": "a27ce6fbcba8a2bf5711642519dfe9df2dbc0cf7f770fb5b50835974f5117e11",
    "mixer-other-properties-it.xrgb": "ede790b10a34cffd5ab2b67dc7bfd46146552f725a3a7561269c48c291e4215f",
    "mixer-properties-en.xrgb": "cf6eb7405f01371282dfd34263fbce9ce5e7424712a7937bdf8f3ac6b0b18b61",
    "mixer-properties-it.xrgb": "0d02d13af8873a1a2a19bc87e6b0d01617b2b3daa8c09b716070c95d3f997c49",
    "mixer-recording-properties-en.xrgb": "bcaf1f445b2175259d17d13d64a4bf233f6b751eb6ed31c44f615db8daa754da",
    "mixer-recording-properties-it.xrgb": "d94b926bb05f6017d6b53e04530e71ad86e9d5fa55a91b17cf7f3d3d082ec911",
    "recorder-edit-en.xrgb": "c4a4fe8e42935454a87b046296e87ef0828dfeb6106dd52e2311e0611123c562",
    "recorder-edit-it.xrgb": "c41a140d9b76c855be2321c0b73202627bd7bac6218520bbfe87f75fe3b0932a",
    "recorder-help-en.xrgb": "405200ce011671bf0dd106815f1bab2d4fe989b23ff7ab02781585e689a8bcbb",
    "recorder-help-it.xrgb": "c34f1b3b4d23e57758797c610202f9738f7ffbf15377c62d973e96f9bbfaea7d",
    "recorder-help-menu-en.xrgb": "6601d91e7fbae51247922d0f817a5f725142cade10967cd64de0306ec5290269",
    "recorder-help-menu-it.xrgb": "4e7c03514f17f8578d1b8f76df3f4e68d0435df47385024109004271b4bf6cec",
    "help-recorder-en.xrgb": "1bff141b8d85bf311472ee10ef23d6141b07e1038eaa21a685ce0b4da751fccb",
    "help-recorder-it.xrgb": "ad6554ecbac984101a0037200430c8bcfd30226c6e12a221f7c8b817a302c1e9",
    "mixer-buttons-en.xrgb": "62e7c20c61d0651cef1821a897caab2463d6b44cd3722a333425e51a266ac881",
    "mixer-buttons-it.xrgb": "bfaf044bb2358aeab082ffcc3d63b8dda94fd9513e0c086c949ea4a70be55f7d",
    "mixer-master-advanced-en.xrgb": "63182bb849598efc36a901c2e40637d7a55cf6455ac78758ac36ec48c3bb6946",
    "mixer-master-advanced-it.xrgb": "a05d21121bcc2cdacce701d56599dbe7bb12e6f219ac0fa4bd8ea73bec8ec1d0",
    "mixer-mic-advanced-en.xrgb": "2fdbd30d0a0dcd96bc81ece3a489592eb244cbc8bfc8edc0b3c3130337acb4f2",
    "mixer-mic-advanced-it.xrgb": "4b7dc7403017232639c221065c641853118ca97dbd85985949d47bf12f9fd841",
    "recorder-convert-en.xrgb": "29b57f7bb7009db52deea8d605f13f2b64e26d4151d27e08a7c38791eea0fe87",
    "recorder-convert-it.xrgb": "808dad92105a048513d0353e59d39bfffc0ceb20e45ea49215043b2915d87818",
    "recorder-gsm-selection-en.xrgb": "484c14980f40634e1244df85081fe5769a8004b3f903043dd294c85b0d5b5754",
    "recorder-gsm-selection-it.xrgb": "daca3b305f9db68104a664e7e6b5ecb1a41b9778cb784a0f804955ff0225c243",
    "recorder-properties-en.xrgb": "d81af2d68170975574336ad2edecf051b0a18a342002e4a6d846535271141639",
    "recorder-properties-it.xrgb": "9fef1e035ad0507a446f2f52cc83235c9350984e12e47d6bbd45cb2f1e834bf8",
}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class AccessoriesTests(unittest.TestCase):
    renders = {}

    def run_native(self, name):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=f"acc-{name}-", dir=parent) as temp:
            folder = Path(temp)
            scratch = folder / "scratch"; scratch.mkdir()
            renders = folder / "renders"; renders.mkdir()
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS=os.environ.get("ASAN_OPTIONS", "detect_leaks=1"), HOME=str(scratch))
            binary = folder / name
            if name == "welcome":
                subprocess.run([sys.executable,"-B",str(ROOT/"scripts/l10n.py"),"compile","--out",str(folder/"locale")],check=True,stdout=subprocess.DEVNULL)
                env["CIUKI_LOCALE_DIR"]=str(folder/"locale")
            fixture = folder / "export-input.bmp"
            if name == "viewer":
                original = viewer_fixture(fixture)
                imaging = imaging_fixtures(scratch / "tiffs")
                wang = load("wang_fixtures", ROOT / "tests/host/desktop/wang_fixtures.py")
                wang_page0, wang_long_note = wang.write(scratch / "tiffs")
            sources = [*TESTS[name], *TOOLKIT, f"tests/host/desktop/{name}_test.c"]
            help_flags = ["-I", str(ROOT / "sdk/win32/lz32/mspack"), "-DHAVE_INTTYPES_H=1", "-DSIZEOF_OFF_T=8"] if name == "help" else []
            if name != "keymap":
                sources.append(ACC + "acc.c")
            icons = load("acc_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")   # the guest's /system/icons store
            extra, tail = [*help_flags, *(["-include", str(ROOT / "tests/host/desktop/replay_base.h")] if name == "recorder" else [])], []
            if name == "recorder":
                extra += ["-DW32_HOST_MODEL", "-I", str(ROOT / "sdk/win32/include")]
                tail += [f"-Wl,--wrap={symbol}" for symbol in ("fwrite", "fflush", "fsync", "fclose", "rename")]
            if name == "msconfig":     # <ciuki/recovery.h> of the native SDK; the kernel recovery calls are stubbed
                (folder / "include").mkdir()
                (folder / "include/ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
                extra = [*extra, "-Wno-macro-redefined", "-idirafter", str(folder / "include")]
            if name == "charmap":      # real TrueType faces: the host FreeType build and the sdk/libfont backend
                ft = load("acc_freetype", ROOT / "sdk/freetype/build.py")
                (folder / "include").mkdir()
                (folder / "include/ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
                extra = [*extra, "-I", str(folder / "include"), *ft.includes()]
                tail = [str(ft.host()), "-pthread"]
            if name in ("update", "mixer", "recorder", "help"):
                import runpy
                l10n = runpy.run_path(str(ROOT / "scripts/l10n.py"))
                entries = [e for e in l10n["parse_po"]((ROOT / "apps/accessories/po/it.po").read_text()) if not e.obsolete]
                catalog = folder / "locale/it/LC_MESSAGES/accessories.mo"
                catalog.parent.mkdir(parents=True)
                catalog.write_bytes(l10n["mo_bytes"](entries[0].strs[0], entries[1:]))
                env["CIUKI_LOCALE_DIR"] = str(folder / "locale")
                tail += ["-pthread"]
            if name == "viewer":
                tail += VIEWER_WRAP_FLAGS
                sources += ["tests/host/desktop/scan_fixture.c"]
            subprocess.run([*FLAGS, *icons.defines(), *INCLUDES, *extra, *(str(ROOT / s) for s in sources), *tail, "-lm", "-o", str(binary)],
                           check=True, env=env)
            args = {"viewer": [str(scratch), str(ROOT / "misc/CiukiOS_SplashScreen.png"), str(renders), str(fixture)],
                    "help": [str(scratch), str(renders)], "logview": [str(scratch), str(renders)], "quickview": [str(scratch), str(renders)], "keymap": [],
                    "charmap": [str(ROOT / "assets/fonts/liberation"), str(renders)]}.get(name, [str(renders)])
            if name == "recorder":
                corpus = load("recorder_fixtures", ROOT / "tests/host/desktop/recorder_fixtures.py")
                corpus.generate(scratch / "wavs")
                args.append(str(scratch / "wavs"))
            result = subprocess.run([str(binary), *args], env=env, capture_output=True, text=True)
            # Review frames remain useful when a sanitizer fails its shutdown
            # scan; capture them before asserting the unchanged process status.
            for p in renders.glob("*.xrgb"):
                width, height = map(int, p.with_suffix(".size").read_text().split())
                capture(p.stem, p.read_bytes(), width, height)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS", result.stdout)
            if name == "recorder":
                corpus.verify_exports(scratch / "wavs")
            if name == "viewer":
                self.assertIn("PASS fx-os-viewexport", result.stdout)
                self.assertEqual(fixture.read_bytes(), original)
                self.check_viewer_exports(scratch, fixture)
                from PIL import Image
                for name, expected in imaging.items():
                    with Image.open(scratch / "tiffs" / name) as actual:
                        self.assertEqual(actual.size, expected.size, name)
                        if "jpeg-" in name:
                            # Different JPEG decoders (stb_image here, libjpeg
                            # in Pillow) differ by IDCT and upsampling rounding.
                            diff = [abs(a - b) for a, b in zip(actual.convert("RGB").tobytes(), expected.tobytes())]
                            self.assertLess(sum(diff) / len(diff), 1.5, name)
                            self.assertLessEqual(max(diff), 24, name)
                        else:
                            self.assertEqual(actual.convert("RGB").tobytes(), expected.tobytes(), name)
                with Image.open(scratch / "tiffs" / "annotated.tif") as annotated:
                    self.assertEqual(annotated.n_frames, 2)
                    self.assertEqual(annotated.size, (97, 139))
                    marks = wang.parse(bytes(annotated.tag_v2[32932]))
                    annotated.seek(1)
                    self.assertEqual(annotated.size, (11, 17))
                    self.assertEqual(annotated.convert("RGB").getpixel((0, 0)), (20, 80, 160))
                    self.assertNotIn(32932, annotated.tag_v2)
                self.check_wang(wang, marks, scratch / "tiffs", wang_page0, wang_long_note)
                import shutil
                if shutil.which("gs"):
                    for kind, pages in (("all", 2), ("range", 1)):
                        output = scratch / f"print-{kind}-%d.png"
                        subprocess.run(["gs", "-q", "-dSAFER", "-dBATCH", "-dNOPAUSE", "-sDEVICE=png16m", "-r36",
                                        f"-sOutputFile={output}", str(scratch / "tiffs" / f"printed-{kind}.ps")],
                                       check=True, capture_output=True, timeout=30)
                        images = sorted(scratch.glob(f"print-{kind}-*.png"))
                        self.assertEqual(len(images), pages)
                        with Image.open(images[-1]) as printed:
                            self.assertEqual(printed.size, (306, 396))
                            self.assertEqual(printed.getpixel((153, 198)), (20, 80, 160))
                    print("PASS independent Ghostscript: 2-page print, page range, paper geometry and RGB pixels")
                else:
                    print("SKIP independent PostScript interpreter: Ghostscript unavailable")
            # The tests write the recent list only under the scratch HOME.
            self.assertFalse((Path.home() / "recent.lst").exists() and name in ("viewer", "help") and
                             (Path.home() / "recent.lst").stat().st_mtime > binary.stat().st_mtime)
            return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(renders.glob("*.xrgb"))}

    def check_wang(self, wang, marks, folder, page0, long_note):
        """fx-bc-ax9: the Viewer's tag 32932 blocks, read by the independent
        Python parser of the eiStream layout."""
        from PIL import Image
        self.assertEqual([m["type"] for m in marks], [wang.LINE, wang.HOLLOW, wang.TEXT])
        self.assertEqual(marks[1]["bounds"], (4, 4, 91, 36))
        self.assertEqual(marks[2]["text"], b"Reviewed")
        self.assertEqual(marks[2]["face"], b"Arial")
        self.assertTrue(all(m["visible"] == 1 and m["reserved4"] == 0x0FF83F and m["color1"] == 0xFF0000 for m in marks))
        self.assertEqual(len(marks[0]["points"]), 2)
        original = wang.parse(page0)
        with Image.open(folder / "wang-out.tif") as saved:
            self.assertEqual(saved.n_frames, 3)
            out = wang.parse(bytes(saved.tag_v2[32932]))
            saved.seek(1)
            self.assertNotIn(32932, saved.tag_v2)
            saved.seek(2)
            self.assertEqual(bytes(saved.tag_v2[32932]), wang.sixteen_bit())
        types = [m["type"] for m in out]
        self.assertEqual(types.count(wang.STAMP), 0)
        self.assertEqual(types.count(wang.FREEHAND), 2)
        # Untouched marks keep their attribute record and every other block.
        for before in original:
            if before["type"] in (wang.STAMP,) or (before["type"] == wang.FILLED and not before["highlight"]):
                continue
            match = [m for m in out if m["record"] == before["record"]]
            self.assertEqual(len(match), 1, before["type"])
            kept = [(n, v) for n, v in before["blocks"] if n != b"OiIndex"]
            self.assertEqual([(n, v) for n, v in match[0]["blocks"] if n != b"OiIndex"], kept, before["type"])
        moved = [m for m in out if m["type"] == wang.FILLED and not m["highlight"]]
        self.assertEqual(len(moved), 1)
        self.assertEqual(moved[0]["bounds"], (45, 43, 66, 54))
        self.assertEqual(moved[0]["record"][20:], [m for m in original if m["type"] == wang.FILLED and not m["highlight"]][0]["record"][20:])
        note = [m for m in out if m["type"] == wang.NOTE][0]
        self.assertEqual(note["text"], long_note)
        self.assertEqual(sorted(int(v) for m in out for n, v in m["blocks"] if n == b"OiIndex" for v in [v.rstrip(b"\0")]),
                         list(range(len(out))))
        print(f"Wang annotations: independent parser read {len(marks)} + {len(out)} marks; kept records and blocks verified")

    def check_viewer_exports(self, scratch, fixture):
        """Pillow's PNG reader and libjpeg decode Viewer output independently
        of the application's stb decoder and Paint's fixtures."""
        from PIL import Image
        with Image.open(fixture) as source:
            rotated = source.transpose(Image.Transpose.ROTATE_270).convert("RGB")
        reference = rotated.tobytes()
        for name, kind in (("rotated.png", "PNG"), ("rotated.bmp", "BMP"), ("ui.png", "PNG"),
                           ("ui.jpg", "JPEG"), ("ui.bmp", "BMP"), ("ui-alias.JpEg", "JPEG"),
                           ("low.jpg", "JPEG"), ("high.jpeg", "JPEG")):
            with Image.open(scratch / name) as output:
                self.assertEqual(output.format, kind)
                self.assertEqual(output.size, (31, 47))
                actual = output.convert("RGB").tobytes()
                if kind != "JPEG": self.assertEqual(actual, reference, name)
                else:
                    mae = sum(abs(a - b) for a, b in zip(actual, reference)) / len(reference)
                    self.assertLess(mae, 50 if name == "low.jpg" else 6, name)
        def error(name):
            with Image.open(scratch / name) as im:
                data = im.convert("RGB").tobytes()
            return sum((a - b) ** 2 for a, b in zip(data, reference)) / len(reference)
        low, high = error("low.jpg"), error("high.jpeg")
        self.assertLess(high, low * 0.7)
        self.assertGreater((scratch / "high.jpeg").stat().st_size, (scratch / "low.jpg").stat().st_size)
        self.assertEqual(list(scratch.glob("*.??????")), [])  # no sibling stages remain
        self.assertFalse((scratch / "mismatch.jpg").exists())
        self.assertFalse((scratch / "cancel.png").exists())
        print(f"Viewer exports: exact rotated PNG/BMP; JPEG MSE low={low:.3f}, high={high:.3f}; dimensions 31x47; no stages")

    def check_renders(self, actual):
        for name, digest in actual.items():
            self.assertIn(name, RENDERS)
            if RENDERS[name] != "PIN-FROM-FIRST-RUN":
                self.assertEqual(digest, RENDERS[name], name)

    def test_calc(self): self.check_renders(self.run_native("calc"))
    def test_clock(self): self.check_renders(self.run_native("clock"))
    def test_viewer(self): self.check_renders(self.run_native("viewer"))

    def test_viewer_native_replacement(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="viewer-fat-", dir=parent) as temp:
            folder = Path(temp)
            binary = folder / "viewer-fat"
            sources = ["apps/accessories/viewer_model.c", "apps/accessories/viewer_stb.c", "apps/accessories/acc.c",
                       "src/kernel/fs/fs_port.c", "src/kernel/fs/blkreq.c", "src/kernel/fs/cache.c",
                       "src/kernel/fs/path.c", "src/kernel/fs/fat.c", "tests/host/desktop/viewer_fat_test.c"]
            env = dict(os.environ, ASAN_OPTIONS=os.environ.get("ASAN_OPTIONS", "detect_leaks=1"))
            subprocess.run([*FLAGS, *INCLUDES, "-DFS_HOST", "-pthread", "-I", str(ROOT / "src/kernel/fs"),
                            *(str(ROOT / s) for s in sources), "-Wl,--wrap=rename", "-Wl,--wrap=remove",
                            "-Wl,--wrap=mkstemp", "-lm", "-o", str(binary)],
                           check=True, env=env)
            result = subprocess.run([str(binary), str(folder / "picture.png"),
                                    *([os.environ["CIUKI_VIEWER_LATE_PUBLISH"]] if os.environ.get("CIUKI_VIEWER_LATE_PUBLISH") else [])],
                                    env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS native FAT Viewer", result.stdout)
            self.assertEqual(list(folder.glob("picture.png.??????")), [])

    def test_help(self): self.check_renders(self.run_native("help"))
    def test_logview(self): self.check_renders(self.run_native("logview"))
    def test_quickview(self): self.check_renders(self.run_native("quickview"))
    def test_mplayer(self): self.run_native("mplayer")   # fx-shotfix1 item 3: keyboard menu access
    def test_mixer(self): self.check_renders(self.run_native("mixer"))
    def test_mixer_queue(self): self.run_native("mixer_queue")
    def test_recorder(self): self.check_renders(self.run_native("recorder"))
    def test_cdplayer(self): self.run_native("cdplayer")
    def test_charmap(self): self.check_renders(self.run_native("charmap"))
    def test_keymap_and_recent(self): self.run_native("keymap")
    def test_dcc(self): self.check_renders(self.run_native("dcc"))
    def test_dunsrv(self): self.check_renders(self.run_native("dunsrv"))   # fx-bc-nw5: Dial-Up Server
    def test_msconfig(self): self.check_renders(self.run_native("msconfig"))   # fx-bc-acc1: Signature Verification, VCM
    def test_update(self): self.check_renders(self.run_native("update"))     # fx-bc-ux1: CiukiOS Update
    def test_welcome(self):
        actual=self.run_native("welcome")
        fixtures={key:value for key,value in actual.items() if key.startswith("setupui-")}
        self.assertEqual(len(fixtures),6)
        pins=ROOT/"tests/host/desktop/welcome-setupui-goldens.json"
        if os.environ.get("CIUKI_RECORD_SETUPUI"):pins.write_text(json.dumps(fixtures,indent=2,sort_keys=True)+"\n")
        self.assertEqual(fixtures,json.loads(pins.read_text()))
        self.check_renders({key:value for key,value in actual.items() if key not in fixtures})

    def test_renders_are_deterministic(self):
        self.assertEqual(self.run_native("calc"), self.run_native("calc"))

    def test_image_programs_are_system_components(self):
        """Every /Programs entry an image recipe installs is a system component in Add/Remove
        Programs (apps/control/programs.c: its names[] list or the launcher catalogue), never a
        removable user program. Fails before fx-hosttriage: mail and telnet (fx-bc-net7) and diskmaint."""
        installed = set()
        for recipe in sorted((ROOT / "scripts").rglob("*.py")):
            installed |= set(re.findall(r'"/Programs/([A-Za-z0-9_.-]+)"', recipe.read_text(errors="replace")))
        self.assertTrue({"mail", "telnet", "diskmaint", "calc"} <= installed)
        programs = (ROOT / "apps/control/programs.c").read_text()
        system = set(re.findall(r'"([^"]+)"', re.search(r'static const char \*const names\[\]=\{(.*?)\};', programs, re.S).group(1)))
        catalog = (ROOT / "apps/desktop/catalog.h").read_text()
        system |= set(re.findall(r'^\s*\{"([a-z0-9-]+)", "', catalog, re.M))
        self.assertEqual(sorted(installed - system), [])

    def test_catalog_registration(self):
        """Every catalog entry is built, installed in its application/helper location and has a system icon: a Tango icon in the theme
        archive or one of the selected Haiku supplements (assets/icons/README.md) in the pinned Haiku archive."""
        catalog = (ROOT / "apps/desktop/catalog.h").read_text()
        entries = re.findall(r'\{"([a-z]+)", "([^"]+)", "([a-z-]+)", ([01]),', catalog)
        names = [e[0] for e in entries]
        # Catalogue order selects defaults: Viewer precedes its Paint alternative.
        self.assertEqual(sorted(names), ["briefcase", "calc", "charmap", "clipbrd", "clock", "dcc", "diskmgmt", "freecell", "gfxdemo", "hearts", "help", "hwreport", "logview", "mail", "mines", "mixer", "mplayer", "msconfig", "music", "netshare", "paint", "printers", "quickview", "recorder", "regedit", "resmeter", "scandisk", "schedtask", "serial", "solitaire", "sysinfo", "sysmon", "telnet", "update", "viewer", "welcome", "wordpad"])
        build = load("acc_build", ROOT / "apps/desktop/build_desktop.py")
        # areatest (fx-area-selftest) is built and installed but has no catalogue row: the desktop starts it for a trial request only.
        self.assertEqual((set(build.ACCESSORIES) | set(build.SYSTOOLS) | {"regedit", "gfxdemo", "hwreport", "printers", "netshare"}) - {"areatest"}, set(names))
        self.assertIn("regedit", build.PROGRAMS)
        image = (ROOT / "scripts/build_image.py").read_text()
        for name in names:
            directory = "System/tests" if name == "gfxdemo" else "Programs"
            self.assertIn(f'"/{directory}/{name}": DESKTOP / "{name}"', image)
        licenses = load("acc_image_licenses", ROOT / "scripts/build_image.py").desktop_license_payloads()
        self.assertEqual(licenses["/system/licenses/stb_image.txt"], ROOT / "third_party/stb/LICENSE")
        listing = subprocess.run(["tar", "tzf", str(ROOT / "assets/icons/upstream/tango-icon-theme-0.8.90.tar.gz")],
                                 check=True, capture_output=True, text=True).stdout
        system_icons = load("acc_system_icons", ROOT / "apps/desktop/system_icons.py")
        haiku, composites = system_icons.SELECTED, system_icons.COMPOSITES
        haiku_listing = set(subprocess.run(["tar", "tzf", str(ROOT / "assets/icons/upstream/haiku-icons.tar.gz")],
                                           check=True, capture_output=True, text=True).stdout.split())
        for _, _, icon, _ in entries:
            if icon in haiku:   # the store's Haiku supplement: native 16/32 and the 64 px source of 22/48
                for size in (16, 32, 64):
                    self.assertIn(f"haiku-icons-master/png/{size}x{size}/{haiku[icon]}.png", haiku_listing, icon)
            else:   # fx-iconaudit: a tango-* composite is two Tango members
                for part in composites.get(icon, (icon,)):
                    self.assertRegex(listing, rf"/32x32/[a-z]+/{re.escape(part)}\.png")
        # File-taking accessories are exactly the ones the desktop passes LAUNCH arguments to.
        # G14: ScanDisk takes a drive root (Check Now on the drive's Tools tab). FM-32: Quick View takes the file it previews.
        self.assertEqual({e[0] for e in entries if e[3] == "1"}, {"briefcase", "clipbrd", "help", "mplayer", "music", "paint", "quickview", "scandisk", "serial", "viewer", "wordpad"})

    def test_stb_provenance(self):
        data = (ROOT / "third_party/stb/stb_image.h").read_bytes()
        self.assertEqual(hashlib.sha256(data).hexdigest(), "aaf6298f81054b7641c54d5d3b192edf285ce0649810ceba8be007f16a2ac0bd")   # upstream 594c2fe3... plus the documented fx-bc-mm STBI_NO_LIBC guard (third_party/stb/README.md)
        self.assertIn(b"ALTERNATIVE A - MIT License", (ROOT / "third_party/stb/LICENSE").read_bytes())
        self.assertEqual(hashlib.sha256((ROOT / "third_party/stb/stb_image_write.h").read_bytes()).hexdigest(),
                         "74784c1a723c8f2004ede16947eb0343f96ee30e1edd55f78beaf3ad0d7dee96")

    def test_image_inventory(self):
        build = load("acc_build_inventory", ROOT / "apps/desktop/build_desktop.py")
        if not (build.OUT / "manifest.json").is_file():
            self.skipTest("run python3 apps/desktop/build_desktop.py first")
        manifest = build.validate_payloads()
        image = load("acc_image", ROOT / "scripts/build_image.py")
        sources, directories, _ = image.desktop_payloads()
        for name in build.ACCESSORIES:
            self.assertIn(name, manifest["elf"])
            self.assertEqual(sources[f"/Programs/{name}"], build.OUT / name)
        self.assertIn("/system/licenses", directories)


if __name__ == "__main__":
    unittest.main()

"""fx-rtfm round 2: the Win32 fixtures of the area self-test's file-interchange and common-dialog checks.

One authored source, src/probes/win32_rtfm/exercise.c (and its .inc files), built fifteen times (RTFM_MODE) into
/System/Win32/Fixtures (builtins.py, fixtures.json):

  rtfm-bitmaps.exe  XF-1  LoadImage(IMAGE_BITMAP, LR_LOADFROMFILE) of BITMAPCOREHEADER 24/4 bpp, BI_RLE8 and BI_RLE4
                          files and a file whose bfOffBits leaves a gap after the colour table
  rtfm-icons.exe    XF-2  RT_ICON/RT_GROUP_ICON images (32 bpp BI_RGB alpha, 16 bpp BI_BITFIELDS, BITMAPV5HEADER,
                          PNG), a CUR file (LoadImage(IMAGE_CURSOR, LR_LOADFROMFILE)) and its RT_CURSOR twin, and a
                          stand-alone three-size .ico (LoadImage(IMAGE_ICON, LR_LOADFROMFILE), round 3)
  rtfm-midi.exe     XF-3  a Standard MIDI File type 2 (two independent songs) through the MCI sequencer
  rtfm-avi.exe      XF-4  four AVI layouts of tests/host/win32/codecs/avi_layouts.py through AVIFile
  rtfm-filedlg.exe  CD-8  GetOpenFileName/GetSaveFileName (Explorer style, hook) on the fixture's scratch folder
  rtfm-edit.exe     KB    fx-t23verify: an EDIT in a dialog that the area self-test types into (input.backspace:
                          Backspace, Ctrl+A/C/V, the keypad digits with NumLock, Esc, Enter); exit 0 when the text is
                          "abcabc123" and Esc reached the dialog once
  rtfm-codecs.exe   MM-8  ACM IMA/MS ADPCM and VfW RLE/Video1/Cinepak, exact decoded samples
  rtfm-winsock.exe  NW-7  both socket DLLs, version negotiation, TCP/UDP loopback exchanges, finite waits
  rtfm-fonts.exe    FT    TrueType pixels, an authored .FON's exact bitmap, linking, Wingdings/Webdings
  rtfm-cliptext.exe CB-3  receives Clipboard42 in an independent EDIT and copies Win32reply42 for a native consumer
  rtfm-mdi.exe     WM/KB actual MDI child cycling/close/system menu and a same-process top-level peer
  rtfm-tray.exe    TB    v1 notification icon tooltip, mouse callbacks, popup menu and attention
  rtfm-multiclip.exe CB  standard/private/registered/delayed formats for native consumers
  rtfm-print.exe   PR    three GDI file-printer jobs in the self-test's private queue
  rtfm-sizing.exe  WM-7  both nondefault tracking bounds supplied through WM_GETMINMAXINFO
  rtfm-loader.exe  W32-1 imports, dynamic export resolution, missing export and module release
  rtfm-console.exe W32-6 console handles, output and authored line input
  rtfm-upper.exe   W32-3 list view, Rich Edit text and SHLWAPI path samples
  rtfm-links.exe   W32-3/10 COM ShellLink creation and persisted field roundtrip
  rtfm-stage.exe   XF-6  authored ZIP payload writes its execution marker beside itself
  rtfm-fault.exe   W32-8 Enter raises a real unhandled invalid-opcode fault
  area-hello16.exe W32-7 pinned existing Open Watcom NE/CRT fixture
  area-stage.zip  XF-6  deterministic deflated stage executable and README

Each program writes its sample files into a scratch folder it creates under the Win32 temporary folder
(GetTempPath, falling back to C:\\WINDOWS\\TEMP) and removes, whatever the result; its exit code is the mask of the
failed sub-checks (bit n = sub-check n, see exercise.c), so BOOT.LOG's "[win32] exit pid=<p> code=<mask>"
names them, as w32core.exe does. The sample bytes are generated here and embedded as a generated header; the
host test tests/host/win32/test_rtfm_fixtures.py reads them back with independent readers (Pillow for BMP, ICO,
CUR and PNG, a Python SMF reader, avi_layouts' own payload table). The fault sample skips scratch creation;
the stage marker is owned and removed by the area driver's scratch transaction."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import io
import re
import struct
import subprocess
import sys
import zipfile
ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

SOURCE = ROOT / 'src/probes/win32_rtfm/exercise.c'
MODES = {'bitmaps': 1, 'icons': 2, 'midi': 3, 'avi': 4, 'filedlg': 5, 'edit': 6,
         'codecs': 7, 'winsock': 8, 'fonts': 9, 'cliptext': 10, 'mdi': 11, 'tray': 12, 'multiclip': 13, 'print': 14, 'sizing': 15,
         'loader': 16, 'console': 17, 'upper': 18, 'links': 19, 'stage': 20, 'fault': 21}
NAMES = {mode: f'rtfm-{mode}.exe' for mode in MODES}
FLAGS = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-O2', '-mno-sse', '-mno-sse2', '-mno-mmx',
         '-mno-80387', '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fno-vectorize',
         '-fno-slp-vectorize', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'src/kernel/include'),
         '-I' + str(ROOT / 'sdk/win32/include')]
# The DLL of every import the source may use (stdcall widths are checked by the host test against the
# pinned Wine 10.0 .spec files, scripts/win32/stub_signatures.py).
DLLS = {
    'kernel32': ('ExitProcess GetTempPathA CreateDirectoryA RemoveDirectoryA CreateFileA WriteFile CloseHandle '
                 'DeleteFileA GetCurrentProcessId GetTickCount GetModuleHandleA SetFileAttributesA '
                 'LoadLibraryA GetProcAddress FreeLibrary GlobalAlloc GlobalFree GlobalLock GlobalUnlock SetEnvironmentVariableA '
                 'GetStdHandle GetConsoleMode ReadConsoleA WriteConsoleA GetModuleFileNameA').split(),
    'gdi32': ('GetObjectA CreateCompatibleDC DeleteDC GetDIBits DeleteObject CreateDIBSection '
              'CreateFontA SelectObject GetTextMetricsA GetTextFaceA TextOutW GetGlyphIndicesW '
              'AddFontResourceA RemoveFontResourceA SetTextColor SetBkColor CreatePalette CreateMetaFileA CloseMetaFile DeleteMetaFile Rectangle CreateDCA StartDocA StartPage EndPage EndDoc AbortDoc TextOutA').split(),
    'user32': ('LoadImageA GetIconInfo DestroyIcon DestroyCursor SendMessageA PostMessageA GetParent '
               'FindWindowExA DialogBoxIndirectParamA EndDialog GetDlgItemTextA GetDlgItem SetFocus SetTimer '
               'RegisterClassA CreateWindowExA DestroyWindow ShowWindow DefWindowProcA GetMessageA TranslateMessage '
               'DispatchMessageA PostQuitMessage KillTimer DefFrameProcA DefMDIChildProcA CreateMDIWindowA '
               'TranslateMDISysAccel LoadIconA FlashWindow OpenClipboard CloseClipboard EmptyClipboard '
               'SetClipboardData RegisterClipboardFormatA SetForegroundWindow CreatePopupMenu AppendMenuA TrackPopupMenu DestroyMenu GetCursorPos GetWindowRect').split(),
    'shell32': ['Shell_NotifyIconA'],
    'winmm': ['mciSendStringA'],
    'avifil32': ('AVIFileInit AVIFileExit AVIFileOpenA AVIFileInfoA AVIFileGetStream AVIStreamLength '
                 'AVIStreamRead AVIStreamRelease AVIFileRelease').split(),
    'comdlg32': 'GetOpenFileNameA GetSaveFileNameA CommDlgExtendedError'.split(),
    'msacm32': ('acmFormatSuggest acmStreamOpen acmStreamPrepareHeader acmStreamConvert '
                'acmStreamUnprepareHeader acmStreamClose').split(),
    'msvfw32': 'ICOpen ICSendMessage ICDecompress ICClose'.split(),
}


# ---- samples -------------------------------------------------------------------------------------------------

def bmp_file(header, palette, bits, gap=b''):
    off = 14 + len(header) + len(palette) + len(gap)
    body = header + palette + gap + bits
    return b'BM' + struct.pack('<IHHI', 14 + len(body), 0, 0, off) + body


def rows24(rows):
    """Top-down rows of (r, g, b) -> bottom-up BGR rows padded to 4 bytes."""
    out = b''
    for row in reversed(rows):
        line = b''.join(bytes((b, g, r)) for r, g, b in row)
        out += line + bytes(-len(line) % 4)
    return out


def rows4(rows):
    out = b''
    for row in reversed(rows):
        line = bytes((row[i] << 4) | (row[i + 1] if i + 1 < len(row) else 0) for i in range(0, len(row), 2))
        out += line + bytes(-len(line) % 4)
    return out


RED, GREEN, BLUE, WHITE, BLACK, YELLOW, CYAN, MAGENTA = (
    (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255), (0, 0, 0), (255, 255, 0), (0, 255, 255), (255, 0, 255))
PALETTE = [BLACK, RED, GREEN, BLUE, WHITE, YELLOW, CYAN, MAGENTA] + [BLACK] * 8


def bitmaps():
    """XF-1: [(file name, bytes, width, height, [(x, y, (r, g, b))] checked pixels, top-down)]."""
    samples = []
    # BITMAPCOREHEADER, 24 bpp: bcSize 12, 16-bit width and height.
    top = [[RED, GREEN, BLUE], [WHITE, BLACK, YELLOW]]
    core24 = bmp_file(struct.pack('<IHHHH', 12, 3, 2, 1, 24), b'', rows24(top))
    samples.append(('core24.bmp', core24, 3, 2, [(x, y, top[y][x]) for y in range(2) for x in range(3)]))
    # BITMAPCOREHEADER, 4 bpp: 16 RGBTRIPLE entries (the core colour table has no reserved byte).
    idx = [[1, 2, 3, 4], [5, 6, 7, 0]]
    triples = b''.join(bytes((b, g, r)) for r, g, b in PALETTE)
    core4 = bmp_file(struct.pack('<IHHHH', 12, 4, 2, 1, 4), triples, rows4(idx))
    samples.append(('core4.bmp', core4, 4, 2, [(x, y, PALETTE[idx[y][x]]) for y in range(2) for x in range(4)]))
    # BI_RLE8 (1), 6 x 3, bottom-up stream: encoded runs, an absolute run (word padded), a delta, end of line,
    # end of bitmap. Pixels a delta skips are not checked (their value is the background, not defined by the file).
    quads = b''.join(bytes((b, g, r, 0)) for r, g, b in PALETTE[:8])
    rle8 = bytes([3, 1, 0, 3, 2, 3, 1, 0, 0, 0,      # bottom row: 1 1 1 | 2 3 1 (absolute, padded) | end of line
                  2, 5, 0, 2, 2, 0, 2, 6, 0, 0,      # middle row: 5 5, delta (+2, 0), 6 6, end of line
                  6, 4, 0, 1])                       # top row: 4 x 6, end of bitmap
    info8 = struct.pack('<IiiHHIIiiII', 40, 6, 3, 1, 8, 1, len(rle8), 2835, 2835, 8, 0)
    pix8 = {(x, 2): PALETTE[[1, 1, 1, 2, 3, 1][x]] for x in range(6)}
    pix8.update({(0, 1): PALETTE[5], (1, 1): PALETTE[5], (4, 1): PALETTE[6], (5, 1): PALETTE[6]})
    pix8.update({(x, 0): PALETTE[4] for x in range(6)})
    samples.append(('rle8.bmp', bmp_file(info8, quads, rle8), 6, 3, sorted((x, y, c) for (x, y), c in pix8.items())))
    # BI_RLE4 (2), 6 x 2: an encoded run of alternating nibbles, an absolute run, end of line, end of bitmap.
    rle4 = bytes([6, 0x12, 0, 0,                     # bottom row: 1 2 1 2 1 2, end of line
                  0, 4, 0x34, 0x12, 2, 0x55, 0, 1])  # top row: 3 4 1 2 (absolute, 2 bytes) 5 5, end of bitmap
    info4 = struct.pack('<IiiHHIIiiII', 40, 6, 2, 1, 4, 2, len(rle4), 2835, 2835, 16, 0)
    quads16 = b''.join(bytes((b, g, r, 0)) for r, g, b in PALETTE)
    pix4 = [(x, 1, PALETTE[[1, 2, 1, 2, 1, 2][x]]) for x in range(6)] + [(x, 0, PALETTE[[3, 4, 1, 2, 5, 5][x]]) for x in range(6)]
    samples.append(('rle4.bmp', bmp_file(info4, quads16, rle4), 6, 2, sorted(pix4)))
    # BITMAPINFOHEADER 24 bpp whose bfOffBits leaves 20 bytes after the header (Wine/Windows honour bfOffBits).
    top = [[CYAN, MAGENTA], [YELLOW, BLUE]]
    gap = bmp_file(struct.pack('<IiiHHIIiiII', 40, 2, 2, 1, 24, 0, 0, 2835, 2835, 0, 0), b'', rows24(top), gap=b'\xaa' * 20)
    samples.append(('offbits.bmp', gap, 2, 2, [(x, y, top[y][x]) for y in range(2) for x in range(2)]))
    return samples


def _and_mask(transparent, size=32):
    """1 bpp AND mask, bottom-up rows padded to 32 bits; transparent(x, y) with y top-down."""
    out = b''
    for y in reversed(range(size)):
        bits = 0
        for x in range(size):
            if transparent(x, y):
                bits |= 1 << (size - 1 - x)
        out += bits.to_bytes(size // 8, 'big') + bytes(-(size // 8) % 4)
    return out


def _ico(kind, images, hotspots=None):
    """ICONDIR (kind 1 icon, 2 cursor) with one entry per (width, height, bpp, data)."""
    out = struct.pack('<HHH', 0, kind, len(images))
    offset = 6 + 16 * len(images)
    body = b''
    for i, (w, h, bpp, data) in enumerate(images):
        planes, bits = (1, bpp) if kind == 1 else hotspots[i]
        out += struct.pack('<BBBBHHII', w & 255, h & 255, 0, 0, planes, bits, len(data), offset + len(body))
        body += data
    return out + body


def _right_transparent(x, y):
    return x >= 16


def icons():
    """XF-2: (icon resources [(name, .ico bytes, (r, g, b) of the opaque left half)], cursor (name, bytes, hotspot))."""
    size = 32
    out = []
    # 32 bpp BI_RGB with alpha: left half opaque red, right half alpha 0 (and AND 1).
    px = b''.join(bytes((0, 0, 255, 255)) if x < 16 else bytes((0, 0, 0, 0)) for y in range(size) for x in range(size))
    dib = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 32, 0, 0, 0, 0, 0, 0) + px + _and_mask(_right_transparent)
    out.append(('alpha32.ico', _ico(1, [(size, size, 32, dib)]), RED))
    # 16 bpp BI_BITFIELDS (3) 5-6-5, the three masks after the BITMAPINFOHEADER: left half green.
    px = b''.join(struct.pack('<H', 0x07E0 if x < 16 else 0) for y in range(size) for x in range(size))
    dib = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 16, 3, 0, 0, 0, 0, 0) + struct.pack('<III', 0xF800, 0x07E0, 0x001F) + \
        px + _and_mask(_right_transparent)
    out.append(('bitfields16.ico', _ico(1, [(size, size, 16, dib)]), GREEN))
    # BITMAPV5HEADER (124 bytes), 32 bpp BI_BITFIELDS with an alpha mask: left half blue.
    v5 = struct.pack('<IiiHHIIiiII', 124, size, size * 2, 1, 32, 3, 0, 0, 0, 0, 0) + \
        struct.pack('<IIII', 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000) + b'sRGB'[::-1] + bytes(36) + bytes(12) + \
        struct.pack('<IIII', 4, 0, 0, 0)
    assert len(v5) == 124
    px = b''.join(bytes((255, 0, 0, 255)) if x < 16 else bytes(4) for y in range(size) for x in range(size))
    out.append(('v5.ico', _ico(1, [(size, size, 32, v5 + px + _and_mask(_right_transparent))]), BLUE))
    # PNG image in the icon directory (Windows Vista layout; CiukiOS USER decodes it, sdk/win32/user32/iconpng.c).
    from PIL import Image
    image = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    for y in range(size):
        for x in range(16):
            image.putpixel((x, y), YELLOW + (255,))
    png = io.BytesIO()
    image.save(png, 'PNG')
    out.append(('png.ico', _ico(1, [(size, size, 32, png.getvalue())]), YELLOW))
    # 1 bpp cursor, hotspot (5, 7): XOR colour index 1 (white) where AND is 0 (left half), transparent elsewhere.
    xor = b''
    for y in reversed(range(size)):
        bits = 0
        for x in range(16):
            bits |= 1 << (size - 1 - x)
        xor += bits.to_bytes(4, 'big')
    dib = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 1, 0, 0, 0, 0, 2, 0) + bytes((0, 0, 0, 0, 255, 255, 255, 0)) + \
        xor + _and_mask(_right_transparent)
    cursor = ('arrow.cur', _ico(2, [(size, size, 1, dib)], hotspots=[(5, 7)]), (5, 7))
    return out, cursor


ORANGE = (255, 128, 0)


def _half_icon(size, rgb):
    """A 32 bpp BI_RGB icon image with alpha: the left half opaque rgb, the right half transparent (AND 1 too)."""
    px = b''.join(bytes((rgb[2], rgb[1], rgb[0], 255)) if x < size // 2 else bytes(4) for y in range(size) for x in range(size))
    return struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 32, 0, 0, 0, 0, 0, 0) + px + \
        _and_mask(lambda x, y: x >= size // 2, size)


def icon_file():
    """fx-rtfm round 3, XF-2: a stand-alone .ico of three sizes (48, 16, 32 in that directory order) for
    LoadImage(IMAGE_ICON, LR_LOADFROMFILE): (name, bytes, [(cx, cy, colour of the entry Wine's
    CURSORICON_FindBestIcon picks)]). cx = cy = 0 without LR_DEFAULTSIZE takes the first entry."""
    sizes = [(48, ORANGE), (16, MAGENTA), (32, CYAN)]
    data = _ico(1, [(n, n, 32, _half_icon(n, rgb)) for n, rgb in sizes])
    return 'multi.ico', data, [(0, 0, ORANGE), (32, 32, CYAN), (16, 16, MAGENTA), (20, 20, MAGENTA), (40, 40, ORANGE)]


def smf_type2():
    """XF-3: a type 2 file of two songs without notes (silent): song 1 sets 250000 us per quarter note and lasts
    96 ticks (250 ms at 96 ticks per quarter note); song 2 has no tempo event, so the tempo resets to 500000 us
    and its 96 ticks last 500 ms. Returns (bytes, [song lengths in ms])."""
    def track(events):
        return b'MTrk' + struct.pack('>I', len(events)) + events
    song1 = bytes([0, 0xFF, 0x51, 3, 0x03, 0xD0, 0x90, 0, 0xB0, 121, 0, 0x60, 0xFF, 0x2F, 0])
    song2 = bytes([0, 0xB0, 7, 100, 0x60, 0xFF, 0x2F, 0])
    return b'MThd' + struct.pack('>IHHH', 6, 2, 2, 96) + track(song1) + track(song2), [250, 500]


def avi_layouts():
    """XF-4: [(file name, bytes, [(kind, length)], [(stream, position, count, payload)])] from avi_layouts.py,
    the generator of the host corpus (tests/host/win32/codecs/test_codecs.py)."""
    sys.path.insert(0, str(ROOT / 'tests/host/win32/codecs'))
    try:
        import avi_layouts as L
    finally:
        sys.path.pop(0)
    V, A, T = b'vids', b'auds', b'txts'
    specs = [('recidx.avi', [V, A], 6, dict(idx='rel', rec=2)),                        # 'rec ' lists, idx1 from movi
             ('opendml.avi', [V, A], 8, dict(segments=(8, 8), opendml=True)),           # RIFF AVI + RIFF AVIX
             ('streams.avi', [V, T, A, T, A, V], 3, dict(junk=True, idx='abs', dup=True)),  # 6 streams, duplicate strh
             ('oddtail.avi', [V], 5, dict(odd_tail=True, strh_len=48))]                 # 48-byte strh, no idx1, odd end
    out = []
    for name, kinds, frames, options in specs:
        streams, order = L.interleaved(kinds, frames)
        data = L.build(kinds, order, **options)
        lengths, reads = [], []
        for number, kind in enumerate(kinds):
            mine = [n for s, n in order if s.number == number]
            unit = 4 if kind == A else 1
            lengths.append(len(mine) * unit)
            stream = streams[number]
            for position, n in enumerate(mine):
                reads.append((number, position * unit, unit, L.payload(stream, n)))
        out.append((name, data, lengths, reads))
    return out


# ---- generated header ----------------------------------------------------------------------------------------

def _array(name, data):
    body = ','.join(str(b) for b in data)
    return f'static const unsigned char {name}[{len(data)}] = {{{body}}};\n'


def _ident(name):
    return 'rtfm_' + re.sub(r'[^0-9A-Za-z]', '_', name)


def raster_font():
    """Authored FNT 2.0 in an NE .FON: A is a stem/top bar, B a diagonal; 3x8, two glyphs.

    No installed face is replaced. The guest adds this unique face with AddFontResourceA (CiukiOS process-local table).
    """
    font = bytearray(118 + 3 * 4)
    struct.pack_into('<H', font, 0, 0x200)
    for offset, value in ((68, 8), (70, 96), (72, 96), (74, 6), (76, 1), (83, 400),
                          (86, 3), (88, 8), (91, 3), (93, 3)):
        struct.pack_into('<H', font, offset, value)
    font[90] = 0x30
    font[95:99] = bytes((65, 66, 0, 0))
    struct.pack_into('<I', font, 105, len(font))
    font.extend(b'CiukiAreaRaster\0')
    struct.pack_into('<I', font, 113, len(font))
    for glyph in range(2):
        struct.pack_into('<HH', font, 118 + 4 * glyph, 3, len(font))
        font.extend((0xe0 if y == 0 else 0x80) if glyph == 0 else 0x80 >> (y % 3) for y in range(8))
    struct.pack_into('<I', font, 2, len(font))
    # NE resource table, shift=0, one RT_FONT entry; same layout as the format reader's host corpus.
    ne = bytearray(128)
    ne[:2] = b'MZ'
    struct.pack_into('<I', ne, 60, 64)
    ne[64:66] = b'NE'
    struct.pack_into('<HH', ne, 100, 64, 88)
    ne.extend(struct.pack('<HHHI', 0, 0x8008, 1, 0))
    ne.extend(struct.pack('<6H', 152, len(font), 0, 0x8001, 0, 0) + b'\0\0')
    assert len(ne) == 152
    return bytes(ne + font)


def header(mode):
    text = f'/* Generated by scripts/win32/rtfm_fixture.py for mode {mode}; do not edit. */\n'
    if mode == 'bitmaps':
        rows = []
        for name, data, w, h, pixels in bitmaps():
            text += _array(_ident(name), data)
            text += f'static const struct rtfm_pixel {_ident(name)}_px[] = {{' + \
                ','.join(f'{{{x},{y},0x{r:02x}{g:02x}{b:02x}u}}' for x, y, (r, g, b) in pixels) + '};\n'
            rows.append(f'{{"{name}",{_ident(name)},sizeof({_ident(name)}),{w},{h},{_ident(name)}_px,{len(pixels)}}}')
        text += 'static const struct rtfm_bitmap rtfm_bitmaps[] = {' + ','.join(rows) + '};\n'
    elif mode == 'icons':
        resources, (name, data, (hx, hy)) = icons()
        rows = [f'{{{100 + i},0x{r:02x}{g:02x}{b:02x}u}}' for i, (_, _, (r, g, b)) in enumerate(resources)]
        text += 'static const struct rtfm_icon rtfm_icons[] = {' + ','.join(rows) + '};\n'
        text += _array('rtfm_cursor_file', data) + f'#define RTFM_CURSOR_NAME "{name}"\n#define RTFM_HOTSPOT_X {hx}\n#define RTFM_HOTSPOT_Y {hy}\n'
        text += '#define RTFM_CURSOR_RESOURCE 200\n'
        name, data, cases = icon_file()
        text += _array('rtfm_icon_file', data) + f'#define RTFM_ICON_FILE_NAME "{name}"\n'
        text += 'static const struct rtfm_icon_case rtfm_icon_cases[] = {' + \
            ','.join(f'{{{cx},{cy},0x{r:02x}{g:02x}{b:02x}u}}' for cx, cy, (r, g, b) in cases) + '};\n'
    elif mode == 'midi':
        data, songs = smf_type2()
        text += _array('rtfm_smf', data) + f'#define RTFM_SONG1_MS {songs[0]}\n#define RTFM_SONG2_MS {songs[1]}\n'
    elif mode == 'avi':
        files, blob, reads = [], b'', []
        for name, data, lengths, chunks in avi_layouts():
            text += _array(_ident(name), data)
            first = len(reads)
            for stream, position, count, payload in chunks:
                reads.append(f'{{{stream},{position},{count},{len(blob)},{len(payload)}}}')
                blob += payload
            text += f'static const unsigned short {_ident(name)}_len[] = {{' + ','.join(map(str, lengths)) + '};\n'
            files.append(f'{{"{name}",{_ident(name)},sizeof({_ident(name)}),{len(lengths)},{_ident(name)}_len,{first},{len(chunks)}}}')
        text += _array('rtfm_avi_payload', blob)
        text += 'static const struct rtfm_avi_read rtfm_avi_reads[] = {' + ','.join(reads) + '};\n'
        text += 'static const struct rtfm_avi rtfm_avis[] = {' + ','.join(files) + '};\n'
    elif mode == 'fonts':
        text += _array('rtfm_raster', raster_font())
    return text


def resource_script(out):
    """The icons fixture's .rc: ICON 100.. and CURSOR 200 from the generated files."""
    resources, (name, data, _) = icons()
    lines = []
    for i, (icon, raw, _) in enumerate(resources):
        (out / icon).write_bytes(raw)
        lines.append(f'{100 + i} ICON "{icon}"')
    (out / name).write_bytes(data)
    lines.append(f'200 CURSOR "{name}"')
    rc = out / 'rtfm-icons.rc'
    rc.write_text('\n'.join(lines) + '\n')
    return rc


def imports(obj):
    """{dll: [name@bytes]} of undefined stdcalls, plus the VFWAPIV cdecl ICDecompress."""
    names = subprocess.run(['llvm-nm', '-u', str(obj)], check=True, capture_output=True, text=True).stdout
    owner = {n: dll for dll, ns in DLLS.items() for n in ns}
    table = {}
    for line in names.split('\n'):
        line = line.strip()
        if not line:
            continue
        m = re.fullmatch(r'U _([A-Za-z][A-Za-z0-9_]*)@(\d+)', line)
        if line == 'U _ICDecompress':   # VFWAPIV is cdecl, Wine msvfw32.spec (24 argument bytes)
            table.setdefault('msvfw32', []).append('ICDecompress')
            continue
        if not m or m.group(1) not in owner:
            raise ValueError(f'rtfm fixture: unexpected import {line!r}')
        table.setdefault(owner[m.group(1)], []).append(f'{m.group(1)}@{m.group(2)}')
    return table


def build_one(mode, out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    generated = out / f'rtfm_{mode}_samples.h'
    generated.write_text(header(mode))
    obj = out / f'rtfm-{mode}.obj'
    subprocess.run(['clang', *FLAGS, f'-DRTFM_MODE={MODES[mode]}', f'-DRTFM_SAMPLES="{generated}"', '-c', str(SOURCE),
                    '-o', str(obj)], check=True)
    inputs = [str(obj)]
    if mode == 'icons':
        res = out / 'rtfm-icons.res'
        subprocess.run(['llvm-rc', '/fo', str(res), str(resource_script(out))], check=True, cwd=out)
        inputs.append(str(res))
    table = imports(obj)
    for dll, names in table.items():
        definition = out / f'rtfm-{mode}-{dll}.def'
        definition.write_text(f'LIBRARY {dll}.dll\nEXPORTS\n' + ''.join(f' {n}\n' for n in sorted(names)))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        inputs.append(str(library))
    image = out / NAMES[mode]
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
                    '/incremental:no', '/base:0x00400000', '/subsystem:' + ('console' if mode == 'console' else 'windows') + ',4.0', '/osversion:4.0',
                    '/out:' + str(image), *inputs], check=True)
    return image, table


def build(out):
    """Build the authored fixtures into `out`; returns [paths]."""
    images = [build_one(mode, out)[0] for mode in MODES]
    images.append(stage_zip(Path(out)))
    from tests.host.win16 import app_fixtures
    tools = app_fixtures.watcom()
    if tools is None:
        raise RuntimeError('area Win16 witness requires the pinned Open Watcom 1.9 toolchain')
    hello = Path(out) / 'area-hello16.exe'
    hello.write_bytes(app_fixtures.build_app(tools, 'hello16').read_bytes())
    images.append(hello)
    return images


def stage_zip(out):
    """Small authored installer-stage corpus, fixed metadata and no private payloads."""
    out = Path(out)
    archive = out / 'area-stage.zip'
    with zipfile.ZipFile(archive, 'w') as z:
        for name, data in [('stage.exe', (out / NAMES['stage']).read_bytes()), ('README.txt', b'Stage42')]:
            entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            entry.create_system = 0
            entry.external_attr = 0x20
            entry.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(entry, data)
    return archive


if __name__ == '__main__':
    for path in build(ROOT / 'build/host/win32/rtfm'):
        print(path)
